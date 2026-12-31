/* Розділи, FAT і NTFS на дисках у пам'яті: обриви живлення, пошкоджені томи. make test (запускати з кореня проєкту) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../part.h"
#include "../vfs.h"
#include "../mem.h"
#include "../inflate.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint8_t *disk; static uint64_t nsect;
static long left = -1;                             /* скільки секторів ще вдасться записати; -1 - без обмежень */
static int rd(void *u, uint64_t l, uint32_t n, void *b) { (void)u; CHECK(l + n <= nsect); memcpy(b, disk + l * 512, (size_t)n * 512); return 0; }
static int wr(void *u, uint64_t l, uint32_t n, const void *b) {
    (void)u; CHECK(l + n <= nsect);
    for (uint32_t i = 0; i < n; i++) { if (!left) return -1; if (left > 0) left--; memcpy(disk + (l + i) * 512, (const uint8_t *)b + i * 512, 512); }
    return 0;
}
static struct blkdev dev = { 0, 1, 0, rd, wr, 0 };
static struct blk whole(uint64_t n) { blk_forget(1); free(disk); disk = calloc(n, 512); CHECK(disk); nsect = dev.sectors = n; struct blk b = { &dev, 0, n }; return b; }

static struct vol vl;
static int mount_(const struct blk *b) {
    memset(&vl, 0, sizeof vl); vl.b = *b;
    int r = fat_mount(&vl);
    if (r == FS_ENOTSUP) r = ntfs_mount(&vl);
    if (!r) CHECK(!vfs_attach("hda1", &vl));
    return r;
}
static void umount_(void) { CHECK(!vfs_detach("hda1")); vl.ops->umount(&vl); }
static int put(const char *p, const char *s) { return vfs_save(p, s, (uint32_t)strlen(s), 0); }
static int has(const char *p, const char *s) { uint8_t *d; uint32_t n; if (vfs_load(p, &d, &n, 1u << 30)) return 0; int ok = n == strlen(s) && !memcmp(d, s, n); kfree(d); return ok; }
#define M "/mnt/hda1"

/* ================= таблиці ================= */
static void tables(void) {
    static struct ptable t; struct blk d = whole(400000); uint64_t a, n;
    CHECK(!part_scan(&d, &t) && t.kind == PT_EMPTY && part_add(&d, PK_FAT32, 0, 0, "", 1) == PE_NOTABLE);
    CHECK(!part_new(&d, PT_GPT, 7) && !part_scan(&d, &t) && t.kind == PT_GPT && t.n == 0 && part_gap(&t, 0, &a, &n) && a == 2048);
    CHECK(part_add(&d, PK_FAT32, 0, 100000, "Перший", 1) == 1 && part_add(&d, PK_FREEDOM, 0, 50000, "two", 2) == 2 && part_add(&d, PK_LINUX, 0, 0, 0, 3) == 3 && part_add(&d, PK_FAT32, 0, 0, 0, 4) == PE_NOSPACE);
    CHECK(!part_scan(&d, &t) && t.n == 3 && !t.damaged && t.p[0].start == 2048 && t.p[0].count == 100352 && !strcmp(t.p[0].name, "Перший") && !strcmp(part_type_name(&t, &t.p[1]), "Freedom OS"));
    disk[512 + 60] ^= 1; blk_forget(1);                            /* головна копія зіпсована - працює запасна, а запис лікує обидві */
    CHECK(!part_scan(&d, &t) && t.n == 3 && t.damaged == 1);
    CHECK(!part_del(&d, 2) && part_del(&d, 2) == PE_NOENT && !part_scan(&d, &t) && t.n == 2 && !t.damaged);
    disk[512 * 2 + 5] ^= 1; disk[(nsect - 1) * 512 + 20] ^= 1; blk_forget(1);      /* обидві зіпсовано: нічого не чіпати */
    CHECK(!part_scan(&d, &t) && t.damaged == 1 && part_add(&d, PK_FAT32, 0, 0, 0, 1) == PE_NOTABLE && part_del(&d, 1) == PE_NOTABLE);
    for (long k = 0; k < 140; k++) {                               /* живлення зникло після k секторів: або стара таблиця, або нова */
        left = -1; CHECK(!part_new(&d, PT_GPT, 9) && part_add(&d, PK_FAT32, 0, 100000, "a", 1) == 1);
        left = k; int r = part_add(&d, PK_FAT32, 0, 100000, "b", 2);
        left = -1; blk_forget(1);
        CHECK(!part_scan(&d, &t) && t.kind == PT_GPT && (t.n == 2 || (t.n == 1 && r < 0)) && t.p[0].start == 2048);
    }

    CHECK(!part_new(&d, PT_MBR, 7) && !part_scan(&d, &t) && t.kind == PT_MBR && !t.n);
    for (int i = 1; i <= 4; i++) CHECK(part_add(&d, i & 1 ? PK_FAT32 : PK_NTFS, 0, 20480, 0, 1) == i);
    CHECK(part_add(&d, PK_FAT32, 0, 2048, 0, 1) == PE_FULL && !part_del(&d, 2) && !part_scan(&d, &t) && t.n == 3 && part_gap(&t, 0, &a, &n) && a == 22528 && n == 20480);
    CHECK(part_gap(&t, 1, &a, &n) && part_add(&d, PK_FAT32, a, 2048, 0, 1) == 2 && !part_scan(&d, &t) && t.p[3].start == a && part_add(&d, PK_FAT32, 7, 0, 0, 1) == PE_NOSPACE && !part_del(&d, 2));
    CHECK(part_add(&d, PK_LINUX, 0, 10240, 0, 1) == 2 && !part_retype(&d, 2, PK_FAT32) && !part_scan(&d, &t) && t.p[1].type == 0x0C);
    /* розширений розділ із трьома логічними, зроблений вручну */
    CHECK(!part_new(&d, PT_MBR, 7));
    uint8_t *e = disk + 446; e[4] = 5; wle32(e + 8, 2048); wle32(e + 12, 300000);
    for (uint32_t i = 0; i < 3; i++) {
        uint8_t *s = disk + (2048 + i * 50000) * 512;
        s[446 + 4] = (uint8_t)(0x80 + i); wle32(s + 446 + 8, 63); wle32(s + 446 + 12, 40000);
        if (i < 2) { s[462 + 4] = 5; wle32(s + 462 + 8, (i + 1) * 50000); wle32(s + 462 + 12, 40063); }
        s[510] = 0x55; s[511] = 0xAA;
    }
    blk_forget(1);
    CHECK(!part_scan(&d, &t) && t.n == 4 && t.p[0].container && t.p[1].num == 5 && t.p[3].num == 7 && t.p[3].start == 2048 + 100000 + 63);
    CHECK(part_del(&d, 1) == PE_BUSY && !part_del(&d, 6) && !part_scan(&d, &t) && t.n == 3 && t.p[2].num == 6 && t.p[2].type == 0x82);
    CHECK(!part_del(&d, 5) && !part_scan(&d, &t) && t.n == 2 && t.p[1].num == 5 && t.p[1].type == 0x82 && !part_del(&d, 5) && !part_del(&d, 1) && !part_scan(&d, &t) && !t.n);
    wle32(disk + 2048 * 512 + 462 + 8, 0); disk[446 + 4] = 5; wle32(disk + 446 + 8, 2048); wle32(disk + 446 + 12, 300000); disk[2048 * 512 + 462 + 4] = 5; blk_forget(1);      /* ланцюжок веде сам на себе */
    CHECK(!part_scan(&d, &t) && t.n == 1);
    srand(1);
    for (int k = 0; k < 6000; k++) {                               /* сміття в таблицях */
        if (k % 50 == 0) { CHECK(!part_new(&d, k % 100 ? PT_GPT : PT_MBR, (uint32_t)k + 1)); for (int i = 0; i < 3; i++) part_add(&d, i, 0, 20480, "x", (uint32_t)k); }
        for (int i = rand() % 4; i >= 0; i--) disk[(rand() % 3 ? (size_t)(rand() % 2048) : (size_t)(rand() % 20000))] = (uint8_t)rand();
        blk_forget(1);
        if (!part_scan(&d, &t)) { for (int i = 0; i < t.n; i++) CHECK(t.p[i].start < nsect && t.p[i].count <= nsect - t.p[i].start); for (int i = 0; part_gap(&t, i, &a, &n); i++) CHECK(a + n <= nsect); }
        part_del(&d, rand() % 8); part_add(&d, 0, 0, 2048, "y", 5);
    }
    printf("mbr, gpt ok\n");
}

/* ================= FAT ================= */
/* Незалежна від fat.c перевірка тому FAT32/16: копії таблиці однакові, ланцюжки не перетинаються, загублених кластерів - lost */
static uint32_t FS, RES, SPC, NC, BITS, ROOT, RSEC; static uint8_t *seen;
static uint32_t fe(uint32_t c) { const uint8_t *f = disk + (size_t)RES * 512; return BITS == 32 ? le32(f + 4 * c) & 0xFFFFFFF : le16(f + 2 * c) >= 0xFFF7 ? 0xFFFFFF8 : le16(f + 2 * c); }
static uint32_t chain(uint32_t c) { uint32_t n = 0; while (c < 0xFFFFFF8) { CHECK(c >= 2 && c < NC + 2 && !seen[c]); seen[c] = 1; n++; c = fe(c); } return n; }
static void fsck_dir(uint32_t c, int depth) {
    size_t per = c ? SPC * 16 : RSEC * 16;
    CHECK(depth < 20);
    if (c) chain(c);
    for (int end = 0; !end;) {
        const uint8_t *d = disk + (c ? (size_t)(RES + 2 * FS + RSEC + (c - 2) * SPC) : (size_t)(RES + 2 * FS)) * 512;
        for (size_t i = 0; i < per; i++) {
            const uint8_t *e = d + 32 * i;
            if (!e[0]) { end = 1; break; }
            if (e[0] == 0xE5 || (e[11] & 63) == 15 || (e[11] & 8) || e[0] == '.') continue;
            uint32_t f = le16(e + 26) | (BITS == 32 ? le16(e + 20) << 16 : 0), sz = le32(e + 28);
            if (e[11] & 16) { CHECK(f); fsck_dir(f, depth + 1); } else if (f) CHECK(chain(f) == (sz + SPC * 512 - 1) / (SPC * 512)); else CHECK(!sz);
        }
        if (!c || (c = fe(c)) >= 0xFFFFFF8) break;
    }
}
static uint32_t fsck(int clean) {
    const uint8_t *s = disk; uint32_t lost = 0;
    RES = le16(s + 14); SPC = s[13]; RSEC = le16(s + 17) / 16; FS = le16(s + 22) ? le16(s + 22) : le32(s + 36); BITS = le16(s + 22) ? 16 : 32; ROOT = BITS == 32 ? le32(s + 44) : 0;
    uint32_t tot = le16(s + 19) ? le16(s + 19) : le32(s + 32);
    NC = (tot - RES - 2 * FS - RSEC) / SPC;
    if (clean) CHECK(!memcmp(disk + (size_t)RES * 512, disk + (size_t)(RES + FS) * 512, (size_t)FS * 512));
    CHECK(!clean || (BITS == 32 ? le32(disk + (size_t)RES * 512 + 4) & 0x8000000 : le16(disk + (size_t)RES * 512 + 2) & 0x8000));
    seen = calloc(NC + 2, 1);
    fsck_dir(ROOT, 0);
    uint32_t fr = 0;
    for (uint32_t c = 2; c < NC + 2; c++) { if (!fe(c)) fr++; else if (!seen[c]) lost++; }
    if (clean && BITS == 32) CHECK(le32(disk + 512 + 488) == fr);
    free(seen);
    return lost;
}
static void fat(void) {
    char nm[300], v[40]; uint64_t a, b;
    for (int small = 0; small < 2; small++) {
        struct blk d = whole(small ? 40960 : 81920);
        CHECK(!fat_format(&d, "Мій диск", 5) && !fsck(1) && !mount_(&d) && !strcmp(vl.fs, small ? "FAT16" : "FAT32") && !strcmp(vl.label, "МIЙ ДИСК"));
        CHECK(!vfs_create(M "/Тека", FS_DIR) && vfs_create(M "/ТЕКА", FS_DIR) == FS_EEXIST && !put(M "/Тека/Ґанок і їжак.txt", "вміст") && has(M "/тека/ґАНОК І ЇЖАК.TXT", "вміст"));
        CHECK(!put(M "/README.TXT", "1") && !put(M "/readme.txt", "22") && has(M "/README.TXT", "22") && vfs_create(M "/a:b", FS_FILE) == FS_EINVAL && vfs_create(M "/x.", FS_FILE) == FS_EINVAL && vfs_create(M "/нема/x", FS_FILE) == FS_ENOENT);
        CHECK(vfs_remove(M "/Тека", 0, "/") == FS_ENOTEMPTY && vfs_remove(M "/Тека", 1, M "/Тека/глибше") == FS_EBUSY && vfs_remove(M, 1, "/") == FS_EINVAL && vfs_remove("/mnt", 1, "/") == FS_EROFS);
        for (int i = 0; i < 300; i++) { sprintf(nm, M "/Тека/довге ім'я номер %d зі словами", i); sprintf(v, "%d", i); CHECK(!put(nm, v)); }
        for (int i = 0; i < 300; i += 2) { sprintf(nm, M "/Тека/довге ім'я номер %d зі словами", i); CHECK(!vfs_remove(nm, 0, "/")); }
        for (int i = 1; i < 300; i += 2) { sprintf(nm, M "/Тека/довге ім'я номер %d зі словами", i); sprintf(v, "%d", i); CHECK(has(nm, v)); }
        memset(nm, 'w', sizeof nm); memcpy(nm, M "/", sizeof M); nm[sizeof M + 255] = 0; CHECK(!put(nm, "long") && has(nm, "long")); nm[sizeof M + 255] = 'w'; nm[sizeof M + 256] = 0; CHECK(put(nm, "x") == FS_EINVAL);
        struct vlist l; CHECK(!vfs_list(M, &l) && l.n == 3 && !strcmp(l.v[0].name, "Тека") && l.v[0].type == FS_DIR && !strcmp(l.v[1].name, "README.TXT")); vlist_free(&l);
        uint32_t big = 3000000; uint8_t *q = malloc(big), *g; uint32_t n; for (uint32_t i = 0; i < big; i++) q[i] = (uint8_t)(i * 2654435761u >> 24);
        CHECK(!vfs_save(M "/big", q, big, 0) && !vfs_save(M "/big", q, 777, 1) && !vfs_load(M "/big", &g, &n, 1u << 30) && n == big + 777 && !memcmp(g, q, big) && !memcmp(g + big, q, 777)); kfree(g);
        CHECK(!vfs_copy(M "/big", M "/Тека", 0, 0, 0) && !vfs_copy(M "/Тека", M "/копія", 1, 0, 0) && vfs_copy(M "/Тека", M "/Тека/вглиб", 1, 0, 0) == FS_EINVAL && vfs_copy(M "/big", M "/BIG", 0, 0, 0) == FS_EINVAL && has(M "/копія/Ґанок і їжак.txt", "вміст"));
        CHECK(!vfs_load(M "/копія/big", &g, &n, 1u << 30) && n == big + 777 && !memcmp(g, q, big)); kfree(g);
        CHECK(!vfs_copy(M "/Тека", "/Зі диска", 1, 0, 0) && has("/Зі диска/Ґанок і їжак.txt", "вміст") && !vfs_copy("/Зі диска", M "/назад", 1, 0, 0) && has(M "/назад/довге ім'я номер 7 зі словами", "7") && !vfs_remove("/Зі диска", 1, "/"));
        CHECK(!vfs_space(M, &a, &b) && b < a);
        while (!vfs_save(M "/fill", q, big, 1)) { }                /* до останнього кластера */
        CHECK(vfs_save(M "/big", q, big, 0) == FS_ENOSPC && !vfs_load(M "/big", &g, &n, 1u << 30) && n == big + 777); kfree(g);
        umount_(); CHECK(!fsck(1));
        CHECK(!mount_(&d) && !vfs_remove(M "/fill", 0, "/") && !vfs_remove(M "/копія", 1, "/") && !vfs_remove(M "/назад", 1, "/")); umount_(); CHECK(!fsck(1));
        /* обрив живлення на кожному кроці заміни файлу: видно або старий вміст, або новий; найгірше - загублені кластери */
        uint8_t *save = malloc(nsect * 512); memcpy(save, disk, nsect * 512);
        for (long k = 0;; k++) {
            memcpy(disk, save, nsect * 512); blk_forget(1);
            CHECK(!mount_(&d)); left = k;
            int r = vfs_save(M "/README.TXT", q, 5000, 0);
            if (!r) r = vfs_create(M "/новий каталог", FS_DIR);
            if (!r) r = vfs_remove(M "/Тека/довге ім'я номер 7 зі словами", 0, "/");
            left = 0; umount_(); left = -1; blk_forget(1);
            uint32_t lost = fsck(0);
            CHECK(!mount_(&d) && (vl.unclean || !lost));                /* позначено справним - отже, і справді справний */
            CHECK(!vfs_load(M "/README.TXT", &g, &n, 9999) && ((n == 2 && !memcmp(g, "22", 2)) || (n == 5000 && !memcmp(g, q, 5000)))); kfree(g); umount_();
            if (!r) break;
            CHECK(k < 300);
        }
        left = -1; free(q); free(save);
    }
    printf("fat ok\n");
}

/* ================= NTFS ================= */
static uint8_t *image; static uint32_t ilen;
static int same(const char *p, uint32_t n, uint8_t (*f)(uint32_t)) { uint8_t *g; uint32_t k; if (vfs_load(p, &g, &k, 1u << 30)) return 0; int ok = k == n; for (uint32_t i = 0; i < k && ok; i++) ok = g[i] == f(i); kfree(g); return ok; }
static uint8_t f_big(uint32_t i) { return (uint8_t)((i * i >> 7) ^ (i * 31)); }
static uint8_t f_sparse(uint32_t i) { return i >= 300000 && i < 300100 ? 'S' : 0; }
static uint8_t f_frag(uint32_t i) { return i % 1024 < 512 ? (uint8_t)(i / 1024) : 0; }
static void ntfs(void) {
    FILE *f = fopen("tests/ntfs.img.gz", "rb"); static uint8_t z[1 << 20];
    CHECK(f); uint32_t zn = (uint32_t)fread(z, 1, sizeof z, f); fclose(f);
    CHECK((image = gunzip(z, zn, 16u << 20, &ilen)) && ilen == 6u << 20);
    struct blk d = whole(ilen / 512); memcpy(disk, image, ilen);
    CHECK(!mount_(&d) && !strcmp(vl.fs, "NTFS") && !strcmp(vl.label, "Тестовий том") && vl.ro);
    CHECK(has(M "/small.txt", "hello ntfs\n") && has(M "/SMALL.TXT", "hello ntfs\n") && has(M "/empty", "") && has(M "/українська НАЗВА З ґєії.txt", "вміст українською") && has(M "/zip/tiny", "abc"));
    CHECK(has(M "/Case.TXT", "upper") && has(M "/case.txt", "lower") && !has(M "/nope", "") && same(M "/big.bin", 40000, f_big) && same(M "/sparse.bin", 500000, f_sparse) && same(M "/frag.bin", 1024000, f_frag));
    char *t = malloc(200000), nm[60], v[16]; int k = 0; for (int i = 0; i < 4000; i++) k += sprintf(t + k, "рядок %d\n", i);
    CHECK(has(M "/zip/text.txt", t)); free(t);
    struct vlist l; CHECK(!vfs_list(M "/many", &l) && l.n == 200 && !strcmp(l.v[199].name, "file 199.txt")); vlist_free(&l);
    for (int i = 0; i < 200; i++) { sprintf(nm, M "/many/FILE %03d.txt", i); sprintf(v, "%d", i); CHECK(has(nm, v)); }
    CHECK(!vfs_list(M, &l) && l.n == 11 && !strcmp(l.v[2].name, "Порожня тека")); vlist_free(&l);      /* службових $MFT, $Bitmap... не видно */
    uint64_t a, b; CHECK(!vfs_space(M, &a, &b) && b && b < a);
    CHECK(put(M "/x", "1") == FS_EROFS && vfs_create(M "/d", FS_DIR) == FS_EROFS && vfs_remove(M "/small.txt", 0, "/") == FS_EROFS && !vfs_copy(M "/zip", "/zip", 1, 0, 0) && has("/zip/tiny", "abc") && !vfs_remove("/zip", 1, "/"));
    umount_();
    printf("ntfs ok\n");
}

/* ================= пошкоджені томи: жодних падінь і зависань ================= */
static int budget;
static void crawl(const char *p, int depth) {
    struct vlist l; uint8_t *g; uint32_t n; char *q = malloc(VPATH_MAX);
    if (depth < 5 && !vfs_list(p, &l)) {
        for (uint32_t i = 0; i < l.n && budget-- > 0; i++) {
            if (strlen(p) + strlen(l.v[i].name) + 2 > VPATH_MAX) continue;
            sprintf(q, "%s/%s", p, l.v[i].name);
            if (l.v[i].type == FS_DIR) crawl(q, depth + 1); else if (!vfs_load(q, &g, &n, 300000)) kfree(g);
        }
        vlist_free(&l);
    }
    free(q);
}
static void fuzz(void) {
    int up = 0;
    srand(3);
    for (int kind = 0; kind < 3; kind++) {                         /* NTFS, FAT32, FAT16 */
        struct blk d = whole(kind == 0 ? ilen / 512 : kind == 1 ? 70000 : 20480); size_t size = nsect * 512, meta;
        if (!kind) memcpy(disk, image, ilen);
        else {
            CHECK(!fat_format(&d, "f", 1) && !mount_(&d) && !vfs_create(M "/dir", FS_DIR));
            for (int i = 0; i < 40; i++) { char nm[60]; sprintf(nm, M "/dir/довге ім'я %d", i); CHECK(!put(nm, "text")); }
            umount_();
        }
        uint8_t *good = malloc(size); memcpy(good, disk, size);
        uint32_t *hot = malloc(size / 512 * 4), nh = 0;             /* сектори, в яких щось є: туди й цілимось */
        for (size_t s = 0; s < size / 512; s++) for (int i = 0; i < 512; i++) if (disk[s * 512 + (size_t)i]) { hot[nh++] = (uint32_t)s; break; }
        meta = nh;
        for (int k = 0; k < (kind ? 3000 : 5000); k++) {
            uint32_t at[12]; int m = 1 + rand() % 12;
            for (int i = 0; i < m; i++) {
                at[i] = hot[(size_t)rand() % (rand() % 2 ? (meta < 60 ? meta : 60) : meta)];
                uint8_t *s = disk + (size_t)at[i] * 512;
                for (int q = 1 + rand() % 4; q; q--) { int o = rand() % 510; if (rand() % 3) s[o] = (uint8_t)rand(); else if (rand() % 2) wle32(s + (o & ~3) % 508, rand() % 2 ? 0xFFFFFFFFu : (uint32_t)rand() % 70000); else s[o] ^= (uint8_t)(1 << rand() % 8); }
            }
            blk_forget(1);
            if (!mount_(&d)) {
                uint64_t a, b;
                up++; budget = 60; crawl(M, 0); if (rand() % 8 == 0) vfs_space(M, &a, &b);
                if (kind) { put(M "/dir/новий файл", "щось"); vfs_create(M "/нова тека", FS_DIR); if (rand() % 2) vfs_remove(M "/dir", 1, "/"); put(M "/довге ім'я для кореня", "ще"); }
                umount_();
                if (kind) { memcpy(disk, good, size); continue; }      /* записи могли піти будь-куди */
            }
            for (int i = 0; i < m; i++) memcpy(disk + (size_t)at[i] * 512, good + (size_t)at[i] * 512, 512);
        }
        free(good); free(hot);
    }
    printf("damaged volumes ok (%d mounted)\n", up);
}

static void paths(void) {
    char o[VPATH_MAX];
    static const char *const t[][3] = { { "/", "a", "/a" }, { "/a/b", "../c", "/a/c" }, { "/a", "/x//y/./z/", "/x/y/z" }, { "/a", "../../..", "/" }, { "/a/b", "..", "/a" }, { "/", ".", "/" }, { "/mnt/hda1", "Тека/..", "/mnt/hda1" } };
    for (size_t i = 0; i < sizeof t / sizeof t[0]; i++) CHECK(!vfs_abs(t[i][0], t[i][1], o) && !strcmp(o, t[i][2]));
    vfs_parent(o); CHECK(!strcmp(o, "/mnt")); vfs_parent(o); CHECK(!strcmp(o, "/")); vfs_parent(o); CHECK(!strcmp(o, "/"));
    CHECK(!vfs_create("/dir", FS_DIR) && !put("/dir/f", "ram") && has("/dir/f", "ram") && vfs_remove("/dir", 1, "/dir/x") == FS_EBUSY && vfs_copy("/dir", "/dir/in", 1, 0, 0) == FS_EINVAL && !vfs_copy("/dir", "/dir2", 1, 0, 0) && has("/dir2/f", "ram") && !vfs_remove("/dir2", 1, "/") && !vfs_remove("/dir", 1, "/"));
    printf("paths ok\n");
}

int main(void) {
    uint32_t hs = 256u << 20; void *h = aligned_alloc(16, hs);
    heap_init(h, hs); fs_init();
    struct heap_stats s0, s1;
    paths(); tables();
    heap_get_stats(&s0);
    fat(); ntfs(); fuzz(); kfree(image);
    heap_get_stats(&s1);
    CHECK(s1.used_bytes == s0.used_bytes);                         /* жодних витоків, навіть на пошкоджених томах */
    free(disk); free(h);
    return 0;
}
