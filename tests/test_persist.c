/* Тест збереження: ramdisk з імітацією аварій (живлення зникає під час запису). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../fs.h"
#include "../mem.h"
#include "../persist.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); exit(1); } } while (0)

static uint8_t *disk;
static uint32_t nsect;
static long fail_after = -1;                       /* скільки секторів ще вдасться записати */

static int rd(uint32_t lba, uint32_t n, void *b) {
    if (lba + n > nsect) return -1;
    memcpy(b, disk + (size_t)lba * 512, (size_t)n * 512);
    return 0;
}
static int wr(uint32_t lba, uint32_t n, const void *b) {
    for (uint32_t i = 0; i < n; i++) {
        if (fail_after == 0) return -1;
        if (fail_after > 0) fail_after--;
        memcpy(disk + (size_t)(lba + i) * 512, (const uint8_t *)b + (size_t)i * 512, 512);
    }
    return 0;
}
static void put(const char *path, const char *txt) { CHECK(fs_write_path(0, path, txt, (uint32_t)strlen(txt), 0) == 0); }
static int has(const char *path, const char *txt) {
    int i = fs_resolve(0, path);
    if (i < 0) return 0;
    const struct fs_node *n = fs_get(i);
    return n->size == strlen(txt) && memcmp(n->data, txt, n->size) == 0;
}
static void reboot(void) { fs_init(); }            /* "вимкнули живлення": RAM забута */

int main(void) {
    uint32_t hs = 8u << 20;
    void *hbuf = aligned_alloc(16, hs);
    heap_init(hbuf, hs);
    fs_init();
    nsect = PERSIST_MIN_SECTORS + 100;
    disk = calloc(nsect, 512);
    struct blockdev bd = { nsect, rd, wr }, small = { 100, rd, wr };

    CHECK(persist_attach(&small) == PST_ESIZE);
    CHECK(persist_attach(&bd) == PST_OK);
    CHECK(persist_mount() == PST_ENOFMT && !persist_ready());     /* чистий диск: нічого не читаємо й не пишемо */
    CHECK(persist_sync() == PST_ENOFMT);
    for (size_t i = 0; i < (size_t)nsect * 512; i++) CHECK(disk[i] == 0);

    CHECK(fs_create(0, "/d", FS_DIR) > 0);
    put("/d/a.txt", "AAAA");
    char *big = malloc(60000);
    for (int i = 0; i < 60000; i++) big[i] = (char)('a' + i % 26);
    CHECK(fs_write_path(0, "/big", big, 60000, 0) == 0);
    CHECK(persist_format() == PST_OK && persist_ready() && persist_seq() == 1);

    put("/d/a.txt", "BBBB"); CHECK(persist_sync() == PST_OK);
    put("/d/a.txt", "CCCC"); CHECK(persist_sync() == PST_OK && persist_seq() == 3);

    reboot();
    CHECK(!has("/d/a.txt", "CCCC"));
    CHECK(persist_mount() == PST_OK && persist_seq() == 3);
    CHECK(has("/d/a.txt", "CCCC"));
    int bi = fs_resolve(0, "/big");
    CHECK(bi > 0 && fs_get(bi)->size == 60000 && memcmp(fs_get(bi)->data, big, 60000) == 0);

    /* аварія посеред запису даних */
    put("/d/a.txt", "DDDD");
    fail_after = 2;
    CHECK(persist_sync() != PST_OK);
    fail_after = -1;
    reboot();
    CHECK(persist_mount() == PST_OK && has("/d/a.txt", "CCCC") && persist_seq() == 3);

    /* аварія саме на "комміті" (суперблок): дані записано, а версію не оновлено */
    put("/d/a.txt", "DDDD");
    uint32_t len; uint8_t *sn = fs_snapshot(&len, 512); CHECK(sn);
    fail_after = (long)((len + 511) / 512);
    kfree(sn);
    CHECK(persist_sync() != PST_OK);
    fail_after = -1;
    reboot();
    CHECK(persist_mount() == PST_OK && has("/d/a.txt", "CCCC"));

    /* після невдач синхронізація знову працює */
    put("/d/a.txt", "DDDD");
    fail_after = 2; CHECK(persist_sync() != PST_OK); fail_after = -1;
    CHECK(persist_sync() == PST_OK && persist_seq() == 4);
    reboot();
    CHECK(persist_mount() == PST_OK && has("/d/a.txt", "DDDD"));

    /* пошкодження найновішого слота: береться попередній справний */
    put("/d/a.txt", "EEEE"); CHECK(persist_sync() == PST_OK && persist_seq() == 5);
    uint32_t s0, s1;
    memcpy(&s0, disk + 8, 4); memcpy(&s1, disk + 512 + 8, 4);
    int newest = (int32_t)(s1 - s0) > 0 ? 1 : 0;
    disk[((size_t)PERSIST_DATA_START + (size_t)newest * PERSIST_SLOT_SECTORS) * 512 + 20] ^= 0xFF;
    reboot();
    CHECK(persist_mount() == PST_OK && has("/d/a.txt", "DDDD") && persist_seq() == 4);

    /* пошкоджені обидва слоти: помилка, а файли в RAM не чіпаємо */
    int other = 1 - newest;
    disk[((size_t)PERSIST_DATA_START + (size_t)other * PERSIST_SLOT_SECTORS) * 512 + 20] ^= 0xFF;
    reboot();
    put("/marker", "M");
    CHECK(persist_mount() == PST_ENOFMT);
    CHECK(has("/marker", "M"));

    /* сміття замість образу відхиляється */
    uint8_t junk[FS_MAX_NODES * 40 + 4 + 100];
    for (size_t i = 0; i < sizeof junk; i++) junk[i] = (uint8_t)(i * 7 + 1);
    CHECK(fs_restore(junk, sizeof junk) < 0 && has("/marker", "M"));

    free(big); free(disk); free(hbuf);
    printf("persist ok\n");
    return 0;
}
