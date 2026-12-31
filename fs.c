/* Файлова система в оперативній пам'яті: таблиця вузлів (файли й каталоги),
 * дані файлів живуть у купі ядра (kmalloc) і ростуть за потреби. */
#include "fs.h"
#include "mem.h"
#include "klib.h"

static struct fs_node nodes[FS_MAX_NODES];
static uint32_t gen = 0;
static int priv = 0;                     /* 1 - ядро наповнює /bin, захист вимкнено */                 /* лічильник змін для автозбереження */

static int streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
/* /bin захищений: його не можна ні змінити, ні видалити, ні створити в ньому файл
 * (звичайна операція від імені користувача, програми чи вікна). Перевірка - тут, у файловій системі,
 * тож обійти її не можна ні з терміналу, ні зі стільниці, ні з програми. */
static int streq(const char *a, const char *b);
static int is_protected_i(int idx) {
    if (idx <= 0 || idx >= FS_MAX_NODES || !nodes[idx].type) return 0;
    int a = idx, guard = 0;
    while (nodes[a].parent != 0 && guard++ < FS_MAX_NODES) a = nodes[a].parent;    /* піднімаємось до верхнього рівня */
    return nodes[a].type == FS_DIR && streq(nodes[a].name, "bin");
}
int fs_is_protected(int idx) { return is_protected_i(idx); }
void fs_set_privileged(int on) { priv = on; }

static int is_dir(int i) { return i >= 0 && i < FS_MAX_NODES && nodes[i].type == FS_DIR; }

void fs_init(void) {
    for (int i = 0; i < FS_MAX_NODES; i++) {
        nodes[i].type = 0; nodes[i].data = 0; nodes[i].size = nodes[i].cap = 0;
        nodes[i].name[0] = 0; nodes[i].parent = 0;
    }
    nodes[0].type = FS_DIR;      /* корінь "/": його власний батько */
}

const struct fs_node *fs_get(int idx) {
    return (idx >= 0 && idx < FS_MAX_NODES && nodes[idx].type) ? &nodes[idx] : 0;
}

static int find_child(int dir, const char *name) {
    for (int i = 1; i < FS_MAX_NODES; i++)
        if (nodes[i].type && nodes[i].parent == dir && streq(nodes[i].name, name)) return i;
    return FS_ENOENT;
}

static int next_comp(const char **pp, char *comp) {
    const char *p = *pp;
    while (*p == '/') p++;
    if (!*p) { *pp = p; return 0; }
    int n = 0;
    while (*p && *p != '/') {
        if (n >= FS_NAME_MAX) return -1;
        comp[n++] = *p++;
    }
    comp[n] = 0;
    *pp = p;
    return 1;
}

static int resolve_impl(int cwd, const char *path) {
    int cur = (path[0] == '/') ? 0 : (is_dir(cwd) ? cwd : 0);
    char comp[FS_NAME_MAX + 1];
    const char *p = path;
    for (;;) {
        int r = next_comp(&p, comp);
        if (r == 0) return cur;
        if (r < 0) return FS_EINVAL;
        if (!is_dir(cur)) return FS_ENOTDIR;
        if (streq(comp, ".")) continue;
        if (streq(comp, "..")) { cur = nodes[cur].parent; continue; }
        int c = find_child(cur, comp);
        if (c < 0) return FS_ENOENT;
        cur = c;
    }
}

/* Розбити шлях на каталог-батько (він має існувати) та ім'я останнього компонента. */
static int resolve_parent(int cwd, const char *path, int *parent, char *name) {
    char buf[FS_PATH_MAX];
    int n = 0;
    while (path[n]) {
        if (n >= FS_PATH_MAX - 1) return FS_EINVAL;
        buf[n] = path[n]; n++;
    }
    buf[n] = 0;
    while (n > 1 && buf[n - 1] == '/') buf[--n] = 0;
    if (n == 0 || (n == 1 && buf[0] == '/')) return FS_EINVAL;
    int k = n - 1;
    while (k >= 0 && buf[k] != '/') k--;
    const char *base; int par;
    if (k < 0) { par = cwd; base = buf; }
    else if (k == 0) { par = 0; base = buf + 1; }
    else {
        buf[k] = 0;
        par = fs_resolve(cwd, buf);
        if (par < 0) return par;
        base = buf + k + 1;
    }
    if (!is_dir(par)) return FS_ENOTDIR;
    int l = slen(base);
    if (l < 1 || l > FS_NAME_MAX || streq(base, ".") || streq(base, "..")) return FS_EINVAL;
    for (int i = 0; i <= l; i++) name[i] = base[i];
    *parent = par;
    return 0;
}

static int create_in(int dir, const char *name, int type) {
    int idx = -1;
    for (int i = 1; i < FS_MAX_NODES; i++) if (!nodes[i].type) { idx = i; break; }
    if (idx < 0) return FS_ENOSPC;
    struct fs_node *n = &nodes[idx];
    int l = slen(name);
    for (int i = 0; i <= l; i++) n->name[i] = name[i];
    n->type = (uint8_t)type; n->parent = dir;
    n->data = 0; n->size = n->cap = 0;
    return idx;
}

static int create_impl(int cwd, const char *path, int type) {
    int par; char name[FS_NAME_MAX + 1];
    int r = resolve_parent(cwd, path, &par, name);
    if (r < 0) return r;
    if (!priv && is_protected_i(par)) return FS_EPERM;
    if (find_child(par, name) >= 0) return FS_EEXIST;
    return create_in(par, name, type);
}

static int write_impl(int idx, const void *data, uint32_t n, int append) {
    if (idx < 0 || idx >= FS_MAX_NODES || !nodes[idx].type) return FS_ENOENT;
    struct fs_node *f = &nodes[idx];
    if (f->type != FS_FILE) return FS_EISDIR;
    if (!priv && is_protected_i(idx)) return FS_EPERM;
    uint32_t base = append ? f->size : 0;
    if (n > FS_MAX_FILE - base) return FS_ENOSPC;
    uint32_t need = base + n;
    if (need > f->cap) {
        uint32_t nc = f->cap ? f->cap : 64;
        while (nc < need) nc *= 2;
        if (nc > FS_MAX_FILE) nc = FS_MAX_FILE;
        uint8_t *nd = kmalloc(nc);
        if (!nd) return FS_ENOSPC;
        if (base) memcpy(nd, f->data, base);
        if (f->data) kfree(f->data);
        f->data = nd; f->cap = nc;
    }
    if (n) memmove(f->data + base, data, n);
    f->size = need;
    return 0;
}

static int write_path_impl(int cwd, const char *path, const void *data, uint32_t n, int append) {
    int idx = fs_resolve(cwd, path);
    if (idx == FS_ENOENT) idx = fs_create(cwd, path, FS_FILE);
    if (idx < 0) return idx;
    return fs_write(idx, data, n, append);
}

static int remove_impl(int cwd, const char *path, int cwd_now) {
    int idx = fs_resolve(cwd, path);
    if (idx < 0) return idx;
    if (idx == 0) return FS_EINVAL;
    if (!priv && is_protected_i(idx)) return FS_EPERM;
    for (int a = cwd_now;; a = nodes[a].parent) {       /* не видаляти поточний каталог і його предків */
        if (a == idx) return FS_EBUSY;
        if (a == 0) break;
    }
    if (nodes[idx].type == FS_DIR) {
        for (int i = 1; i < FS_MAX_NODES; i++)
            if (nodes[i].type && nodes[i].parent == idx) return FS_ENOTEMPTY;
    }
    if (nodes[idx].data) kfree(nodes[idx].data);
    nodes[idx].data = 0; nodes[idx].size = nodes[idx].cap = 0; nodes[idx].type = 0;
    return 0;
}

static int copy_impl(int cwd, const char *src, const char *dst) {
    int s = fs_resolve(cwd, src);
    if (s < 0) return s;
    if (nodes[s].type != FS_FILE) return FS_EISDIR;
    int d = fs_resolve(cwd, dst), t;
    if (d >= 0 && !priv && is_protected_i(d)) return FS_EPERM;     /* копіювати в /bin не можна */
    if (d >= 0 && nodes[d].type == FS_DIR) {            /* копіювати всередину каталогу */
        t = find_child(d, nodes[s].name);
        if (t < 0) t = create_in(d, nodes[s].name, FS_FILE);
        else if (nodes[t].type == FS_DIR) return FS_EISDIR;
    } else if (d >= 0) t = d;
    else if (d == FS_ENOENT) t = fs_create(cwd, dst, FS_FILE);
    else return d;
    if (t < 0) return t;
    if (t == s) return FS_EINVAL;
    return fs_write(t, nodes[s].data, nodes[s].size, 0);
}

int fs_path(int idx, char *buf, int n) {
    int chain[32], depth = 0;
    for (int a = idx; a != 0 && depth < 32; a = nodes[a].parent) chain[depth++] = a;
    int p = 0;
    if (depth == 0) { if (n < 2) return -1; buf[0] = '/'; buf[1] = 0; return 0; }
    while (depth > 0) {
        const char *nm = nodes[chain[--depth]].name;
        if (p + 1 + slen(nm) >= n) return -1;
        buf[p++] = '/';
        while (*nm) buf[p++] = *nm++;
    }
    buf[p] = 0;
    return 0;
}

const char *fs_strerror(int e) {
    switch (e) {
    case FS_ENOENT: return "No such file or directory";
    case FS_EEXIST: return "Already exists";
    case FS_ENOTDIR: return "Not a directory";
    case FS_EISDIR: return "Is a directory";
    case FS_ENOSPC: return "No space left";
    case FS_EINVAL: return "Invalid argument";
    case FS_ENOTEMPTY: return "Directory not empty";
    case FS_EBUSY: return "Directory in use (cd out first)";
    case FS_EPERM: return "Permission denied (/bin is read-only)";
    case FS_EIO: return "Disk read or write error";
    case FS_EROFS: return "Read-only (NTFS volumes and protected files can't be changed)";
    case FS_ENOTSUP: return "Not supported (link, encrypted or cloud file, unknown file system)";
    case FS_ECORRUPT: return "The file system is damaged";
    case FS_ETOOBIG: return "File is too big";
    case FS_ENOMEM: return "Out of memory";
    case FS_EINTR: return "Cancelled";
    default: return "Unknown error";
    }
}

static void remove_rec(int idx) {                 /* без перевірок: їх робить remove_tree_impl */
    if (nodes[idx].type == FS_DIR)
        for (int i = 1; i < FS_MAX_NODES; i++)
            if (nodes[i].type && nodes[i].parent == idx && i != idx) remove_rec(i);
    if (nodes[idx].data) kfree(nodes[idx].data);
    nodes[idx].data = 0; nodes[idx].size = nodes[idx].cap = 0; nodes[idx].type = 0;
}

static int remove_tree_impl(int cwd, const char *path, int cwd_now) {
    int idx = resolve_impl(cwd, path);
    if (idx < 0) return idx;
    if (idx == 0) return FS_EINVAL;
    if (!priv && is_protected_i(idx)) return FS_EPERM;
    for (int a = cwd_now;; a = nodes[a].parent) {         /* не видаляти поточний каталог і його предків */
        if (a == idx) return FS_EBUSY;
        if (a == 0) break;
    }
    remove_rec(idx);
    return 0;
}

/* ---- публічний API: файлова система доступна і шеллу, і системним викликам процесів,
 * тож кожну операцію виконуємо з вимкненими перериваннями (вкладені виклики безпечні) ---- */
int fs_resolve(int cwd, const char *path) {
    uint32_t f = irq_save(); int r = resolve_impl(cwd, path); irq_restore(f); return r;
}
int fs_create(int cwd, const char *path, int type) {
    uint32_t f = irq_save(); int r = create_impl(cwd, path, type); if (r >= 0) gen++; irq_restore(f); return r;
}
int fs_write(int idx, const void *data, uint32_t n, int append) {
    uint32_t f = irq_save(); int r = write_impl(idx, data, n, append); if (r >= 0) gen++; irq_restore(f); return r;
}
int fs_write_path(int cwd, const char *path, const void *data, uint32_t n, int append) {
    uint32_t f = irq_save(); int r = write_path_impl(cwd, path, data, n, append); if (r >= 0) gen++; irq_restore(f); return r;
}
int fs_remove(int cwd, const char *path, int cwd_now) {
    uint32_t f = irq_save(); int r = remove_impl(cwd, path, cwd_now); if (r >= 0) gen++; irq_restore(f); return r;
}
int fs_copy(int cwd, const char *src, const char *dst) {
    uint32_t f = irq_save(); int r = copy_impl(cwd, src, dst); if (r >= 0) gen++; irq_restore(f); return r;
}

/* ---- знімок дерева для диска ----
 * Формат FFS3: магія, кількість записів, записи вузлів (12 байт + ім'я), далі вміст файлів підряд за порядком вузлів.
 * Старі формати досі читаємо: FFS2 (1.7) - імена до 27 байт; FFS1 - ще й без кількості, записів завжди 64. */
struct disk_node {
    uint8_t type, pad[3];
    int32_t parent;
    uint32_t size;
    char name[];
};
#define REC(name) (12u + (name))
#define FS_IMG_MAGIC 0x33534646u         /* "FFS3" */
#define FS_IMG_OLD2  0x32534646u
#define FS_IMG_OLD   0x31534646u
#define OLD_NAME     28u
#define FS_IMG_HDR(count) (8u + (count) * REC(FS_NAME_MAX + 1u))
#define NODE(base, i, rec) ((struct disk_node *)(uintptr_t)((base) + (uint32_t)(i) * (rec)))

uint32_t fs_generation(void) { return gen; }

uint8_t *fs_snapshot(uint32_t *len, uint32_t align) {
    uint32_t f = irq_save();
    int cnt = 1;                                             /* записи після останнього зайнятого не потрібні */
    for (int i = 0; i < FS_MAX_NODES; i++) if (nodes[i].type) cnt = i + 1;
    uint64_t sum = FS_IMG_HDR((uint32_t)cnt);
    for (int i = 0; i < cnt; i++) if (nodes[i].type == FS_FILE) sum += nodes[i].size;
    if (sum > 0xF0000000u) { irq_restore(f); return 0; }
    uint32_t n = (uint32_t)sum, total = align ? (n + align - 1) / align * align : n;
    uint8_t *b = kmalloc(total);
    if (!b) { irq_restore(f); return 0; }
    memset(b, 0, FS_IMG_HDR((uint32_t)cnt)); memset(b + n, 0, total - n);
    *(uint32_t *)b = FS_IMG_MAGIC; ((uint32_t *)b)[1] = (uint32_t)cnt;
    uint8_t *d = b + FS_IMG_HDR((uint32_t)cnt);
    for (int i = 0; i < cnt; i++) {
        if (!nodes[i].type) continue;
        struct disk_node *q = NODE(b + 8, i, REC(FS_NAME_MAX + 1u));
        q->type = nodes[i].type;
        q->parent = nodes[i].parent;
        q->size = nodes[i].type == FS_FILE ? nodes[i].size : 0;
        memcpy(q->name, nodes[i].name, FS_NAME_MAX + 1);
        if (q->size) { memcpy(d, nodes[i].data, q->size); d += q->size; }
    }
    *len = n;
    irq_restore(f);
    return b;
}

static struct fs_node tmp_nodes[FS_MAX_NODES];

int fs_restore(const uint8_t *b, uint32_t len) {
    if (len < 8) return FS_EINVAL;
    uint32_t magic = *(const uint32_t *)b, old = magic == FS_IMG_OLD, nm = magic == FS_IMG_MAGIC ? FS_NAME_MAX + 1u : OLD_NAME, rec = REC(nm);
    uint32_t cnt32 = old ? 64 : ((const uint32_t *)b)[1];
    if ((!old && magic != FS_IMG_OLD2 && magic != FS_IMG_MAGIC) || cnt32 < 1 || cnt32 > FS_MAX_NODES) return FS_EINVAL;
    uint32_t hdr = (old ? 4 : 8) + cnt32 * rec;
    if (len < hdr) return FS_EINVAL;
    const int cnt = (int)cnt32;
    const uint8_t *recs = b + (old ? 4 : 8);
#define dn(i) (*NODE(recs, i, rec))
    uint64_t need = hdr;
    for (int i = 0; i < cnt; i++) {                          /* 1) перевірка цілісності образу */
        int t = dn(i).type;
        if (t > FS_DIR) return FS_EINVAL;
        if (!t) continue;
        if (dn(i).size > FS_MAX_FILE || (t == FS_DIR && dn(i).size)) return FS_EINVAL;
        if (i == 0) { if (t != FS_DIR || dn(0).parent != 0) return FS_EINVAL; }
        else {
            int p = dn(i).parent;
            if (p < 0 || p >= cnt || p == i || dn(p).type != FS_DIR) return FS_EINVAL;
        }
        int ok = 0;
        for (uint32_t k = 0; k < nm; k++) if (!dn(i).name[k]) { ok = 1; break; }
        if (!ok) return FS_EINVAL;
        need += dn(i).size;
    }
    if (dn(0).type != FS_DIR || need > len) return FS_EINVAL;
    for (int i = 1; i < cnt; i++) {                          /* жодних циклів у дереві */
        if (!dn(i).type) continue;
        int p = i, steps = 0;
        while (p != 0) { p = dn(p).parent; if (++steps > cnt) return FS_EINVAL; }
    }
    const uint8_t *d = b + hdr;                              /* 2) будуємо нове дерево окремо */
    for (int i = 0; i < FS_MAX_NODES; i++) {
        struct fs_node *n = &tmp_nodes[i];
        n->type = 0; n->data = 0; n->size = n->cap = 0; n->parent = 0; n->name[0] = 0;
        if (i >= cnt || !dn(i).type) continue;
        n->type = (uint8_t)dn(i).type; n->parent = dn(i).parent;
        memset(n->name, 0, sizeof n->name); memcpy(n->name, dn(i).name, nm);
        if (dn(i).type == FS_FILE && dn(i).size) {
            uint32_t cap = (dn(i).size + 63u) & ~63u;
            n->data = kmalloc(cap);
            if (!n->data) {
                for (int j = 0; j < i; j++) if (tmp_nodes[j].data) kfree(tmp_nodes[j].data);
                return FS_ENOSPC;
            }
            memcpy(n->data, d, dn(i).size);
            n->size = dn(i).size; n->cap = cap;
            d += dn(i).size;
        }
    }
    uint32_t f = irq_save();                                 /* 3) підміна: старе звільняємо */
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (nodes[i].data) kfree(nodes[i].data);
        nodes[i].type = tmp_nodes[i].type; nodes[i].parent = tmp_nodes[i].parent;
        nodes[i].data = tmp_nodes[i].data; nodes[i].size = tmp_nodes[i].size; nodes[i].cap = tmp_nodes[i].cap;
        for (int k = 0; k < FS_NAME_MAX + 1; k++) nodes[i].name[k] = tmp_nodes[i].name[k];
    }
    irq_restore(f);
    return 0;
}
#undef dn
int fs_remove_tree(int cwd, const char *path, int cwd_now) {
    uint32_t f = irq_save(); int r = remove_tree_impl(cwd, path, cwd_now); if (r >= 0) gen++; irq_restore(f); return r;
}
