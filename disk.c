/* Диски, розділи й підключення томів (див. disk.h) */
#include "disk.h"
#include "ata.h"
#include "sched.h"
#include "clock.h"
#include "mem.h"
#include "klib.h"

static struct disk *disks[ATA_DRIVES]; static int ndisks;

/* ---- замок ---- */
static volatile int owner = -1, last = -1, waiter = -1; static volatile uint32_t wait_at; static int depth;
void disk_lock(int on) {
    int me = task_current();
    if (!on) { if (!--depth) owner = -1; return; }
    for (;;) {
        uint32_t f = irq_save();
        /* довге копіювання бере замок раз по раз: хай між шматками поступиться тому, хто чекає (якщо його не зупинили) */
        int yield = last == me && waiter >= 0 && waiter != me && sched_now() - wait_at <= 2;
        int ok = owner == me || (owner < 0 && !yield);
        if (ok) { owner = last = me; depth++; if (waiter == me) waiter = -1; }
        else if (owner >= 0) { waiter = me; wait_at = sched_now(); }
        irq_restore(f);
        if (ok) return;
        if (me == 0) __asm__ volatile("hlt"); else task_sleep(1);      /* шелл присипляти не можна */
    }
}
int disk_owner(void) { return owner; }

static int rd(void *u, uint64_t lba, uint32_t n, void *b) { return ata_read((int)(intptr_t)u, lba, n, b); }
static int wr(void *u, uint64_t lba, uint32_t n, const void *b) { return ata_write((int)(intptr_t)u, lba, n, b); }
static int fl(void *u) { return ata_flush((int)(intptr_t)u); }
static uint32_t seed(void) { static uint32_t s = 0x9E3779B9u; s = (s ^ clock_now_unix()) * 16777619u + sched_now(); return s; }

/* ================= огляд ================= */
static const char *foreign(const struct blk *b) {      /* впізнати те, чого не вміємо читати */
    uint8_t s[512];
    if (blk_read(b, 0, 1, s)) return 0;
    if (!memcmp(s + 3, "-FVE-FS-", 8)) return "BitLocker";
    if (!memcmp(s + 3, "EXFAT   ", 8)) return "exFAT";
    if (b->count > 8 && !blk_read(b, 2, 1, s) && le16(s + 56) == 0xEF53) return "ext2/3/4";
    if (b->count > 200 && !blk_read(b, 128, 1, s) && !memcmp(s + 64, "_BHRfS_M", 8)) return "Btrfs";
    if (!blk_read(b, 0, 1, s) && !memcmp(s, "XFSB", 4)) return "XFS";
    return 0;
}
static void look(struct disk *d, struct dview *v, const char *type) {      /* що в розділі; відоме - підключити */
    v->what = type; v->state = DV_UNKNOWN;
    if (storage_magic(&v->b)) { v->state = DV_FREEDOM; v->what = "Freedom OS"; return; }
    memset(&v->vol, 0, sizeof v->vol); v->vol.b = v->b;
    int r = fat_mount(&v->vol);
    if (r == FS_ENOTSUP) r = ntfs_mount(&v->vol);
    if (!r) {
        v->what = v->vol.fs; v->state = DV_MOUNTED;
        if (vfs_attach(v->name, &v->vol)) { v->vol.ops->umount(&v->vol); v->state = DV_UNKNOWN; }
        return;
    }
    if (r != FS_ENOTSUP) { v->state = DV_BAD; if (v->vol.fs) v->what = v->vol.fs; }
    else { const char *f = foreign(&v->b); if (f) v->what = f; }
    (void)d;
}
static int close_all(struct disk *d) {
    for (int i = 0; vfs_mount(i); i++) if (vfs_mount(i)->busy) return FS_EBUSY;
    for (int i = 0; i < d->nv; i++) if (d->v[i].state == DV_MOUNTED) { vfs_detach(d->v[i].name); d->v[i].vol.ops->umount(&d->v[i].vol); d->v[i].state = DV_NONE; }
    d->nv = 0;
    return 0;
}
static int scan(struct disk *d) {
    int r = close_all(d);
    if (r) return r;
    blk_forget(d->dev.id);
    d->io_error = part_scan(&d->b, &d->t) != 0;
    if (d->io_error) return 0;
    if (d->t.kind == PT_EMPTY) {
        struct dview *v = &d->v[d->nv++];
        memset(v, 0, sizeof *v);
        ks_cpy(v->name, d->name, sizeof v->name); v->b = d->b;
        look(d, v, 0);
        if (v->state == DV_UNKNOWN && !v->what) d->nv = 0;      /* порожній диск */
        return 0;
    }
    for (int i = 0; i < d->t.n; i++) {
        const struct part *p = &d->t.p[i]; struct dview *v = &d->v[d->nv++];
        memset(v, 0, sizeof *v);
        ks_cpy(v->name, d->name, sizeof v->name); ks_catu(v->name, (uint32_t)p->num, sizeof v->name);
        v->num = p->num; v->b.d = &d->dev; v->b.start = p->start; v->b.count = p->count;
        if (p->container) v->what = "Extended"; else look(d, v, part_type_name(&d->t, p));
    }
    return 0;
}
int disk_init(void) {
    vfs_lock = disk_lock; vol_clock = clock_local;
    ata_init();
    for (int i = 0; i < ATA_DRIVES; i++) {
        struct disk *d = ata_sectors(i) ? kmalloc(sizeof *d) : 0;
        if (!d) continue;
        memset(d, 0, sizeof *d);
        d->name[0] = 'h'; d->name[1] = 'd'; d->name[2] = (char)('a' + i);
        d->model = ata_model(i);
        d->dev.u = (void *)(intptr_t)i; d->dev.id = i + 1; d->dev.sectors = ata_sectors(i); d->dev.rd = rd; d->dev.wr = wr; d->dev.flush = fl;
        d->b.d = &d->dev; d->b.count = d->dev.sectors;
        disks[ndisks++] = d;
        disk_lock(1); scan(d); disk_lock(0);
    }
    return ndisks;
}
struct disk *disk_get(int i) { return i >= 0 && i < ndisks ? disks[i] : 0; }
struct disk *disk_named(const char *n) { for (int i = 0; i < ndisks; i++) if (ks_eq(disks[i]->name, n)) return disks[i]; return 0; }
struct dview *disk_view(const char *n, struct disk **o) {
    for (int i = 0; i < ndisks; i++) for (int k = 0; k < disks[i]->nv; k++) if (ks_eq(disks[i]->v[k].name, n)) { if (o) *o = disks[i]; return &disks[i]->v[k]; }
    return 0;
}

/* ================= зміни ================= */
int disk_busy_with(const struct disk *d, int num) {
    struct blk s;
    if (!storage_where(&s) || s.d != &d->dev) return 0;
    if (num < 0) return 1;
    for (int i = 0; i < d->nv; i++) if (d->v[i].num == num) return d->v[i].b.start == s.start;
    return 0;
}
static int pe(int r) { return r < 0 ? r - 100 : r; }
static int done(struct disk *d, int r) { int e = scan(d); disk_lock(0); return r ? r : e; }

int disk_table(struct disk *d, int kind) {
    if (disk_busy_with(d, -1)) storage_release();     /* до замка: запис файлів міг саме тривати */
    disk_lock(1);
    int r = close_all(d);
    if (r) { disk_lock(0); return r; }
    return done(d, pe(part_new(&d->b, kind, seed())));
}
int disk_add(struct disk *d, int what, uint64_t at, uint64_t mb, const char *name) {
    disk_lock(1);
    int r = close_all(d);
    if (r) { disk_lock(0); return r; }
    r = part_add(&d->b, what, at, mb * 2048, name, seed());
    if (r > 0) {                                      /* сліди старої файлової системи на цьому місці не повинні ожити */
        struct ptable *t = kmalloc(sizeof *t);
        if (t && !part_scan(&d->b, t)) for (int i = 0; i < t->n; i++) if (t->p[i].num == r) blk_zero(&d->b, t->p[i].start, 16);
        kfree(t);
    }
    int e = done(d, r < 0 ? pe(r) : 0);
    return e ? e : r;
}
int disk_del(struct disk *d, int num) {
    if (disk_busy_with(d, num)) storage_release();
    disk_lock(1);
    int r = close_all(d);
    if (r) { disk_lock(0); return r; }
    return done(d, pe(part_del(&d->b, num)));
}
int disk_mkfs(struct disk *d, int num, int what, const char *label) {
    struct blk b = d->b; int ok = !num && d->t.kind == PT_EMPTY;
    for (int i = 0; i < d->t.n && num; i++) if (d->t.p[i].num == num && !d->t.p[i].container) { b.start = d->t.p[i].start; b.count = d->t.p[i].count; ok = 1; }
    if (!ok) return pe(PE_NOENT);
    if (what != PK_FAT32 && what != PK_FREEDOM) return FS_ENOTSUP;
    if (what == PK_FREEDOM && b.count < 16384) return FS_ENOSPC;
    if (disk_busy_with(d, num)) storage_release();
    disk_lock(1);
    int r = close_all(d);
    if (r) { disk_lock(0); return r; }
    if (what == PK_FAT32) r = fat_format(&b, label, seed());
    else if (blk_zero(&b, 0, 16)) r = FS_EIO;
    if (!r && num) r = pe(part_retype(&d->b, num, what));
    if (!r && what == PK_FREEDOM) { disk_lock(0); r = storage_use(&b); disk_lock(1); }      /* сховище саме бере замок на кожен запис */
    return done(d, r);
}
const char *disk_strerror(int e) { return e <= -100 ? part_strerror(e + 100) : fs_strerror(e); }
